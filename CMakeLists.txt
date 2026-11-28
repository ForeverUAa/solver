cmake_minimum_required(VERSION 3.21)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64")
set(CMAKE_CXX_VISIBILITY_PRESET hidden)

project(AlignmentSolver VERSION 0.1.0)

add_library(${PROJECT_NAME} SHARED
    main.cpp
    AlignmentSolverRewrite.cpp
    StateSnapshot.cpp
    GdrReader.cpp
    GdrV1.cpp
    SolverOverlay.cpp
)

if (NOT DEFINED ENV{GEODE_SDK})
    message(FATAL_ERROR "Set the GEODE_SDK environment variable")
endif()
add_subdirectory($ENV{GEODE_SDK} ${CMAKE_CURRENT_BINARY_DIR}/geode)
setup_geode_mod(${PROJECT_NAME})
if (MSVC)
    target_link_options(${PROJECT_NAME} PRIVATE /OPT:NOREF)
endif()
