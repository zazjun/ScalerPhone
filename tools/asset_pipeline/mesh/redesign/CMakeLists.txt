cmake_minimum_required(VERSION 3.25)
project(ScalerPhoneRedesignMesh LANGUAGES CXX)

set(NIFLY_SOURCE "" CACHE PATH "Path to the pinned nifly source checkout")
add_subdirectory("${NIFLY_SOURCE}" nifly EXCLUDE_FROM_ALL)

add_executable(ScalerPhoneRedesignMesh BuildHandsetRedesign.cpp)
target_compile_features(ScalerPhoneRedesignMesh PRIVATE cxx_std_20)
target_link_libraries(ScalerPhoneRedesignMesh PRIVATE nifly)
