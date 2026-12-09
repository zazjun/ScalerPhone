cmake_minimum_required(VERSION 3.25)
project(ScalerPhoneMesh LANGUAGES CXX)

set(NIFLY_SOURCE "" CACHE PATH "Path to the pinned nifly source checkout")
add_subdirectory("${NIFLY_SOURCE}" nifly EXCLUDE_FROM_ALL)

add_executable(ScalerPhoneMesh BuildHandset.cpp)
target_compile_features(ScalerPhoneMesh PRIVATE cxx_std_20)
target_link_libraries(ScalerPhoneMesh PRIVATE nifly)
