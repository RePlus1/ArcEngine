cmake_minimum_required(VERSION 3.25)

project(
    ArcEngine
    VERSION 0.1.2
    DESCRIPTION "AI-native game engine for small independent games"
    LANGUAGES C CXX
)

option(ARC_BUILD_EDITOR "Build the Qt-based ArcEditor" ON)
option(ARC_BUILD_PLAYER "Build the SDL-based ArcPlayer" ON)
option(ARC_BUILD_TESTS "Build ArcEngine tests" ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

find_package(glm CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(spdlog CONFIG REQUIRED)
find_package(unofficial-lua CONFIG REQUIRED)
find_package(sol2 CONFIG REQUIRED)
find_package(box2d CONFIG REQUIRED)
find_package(Jolt CONFIG REQUIRED)
find_path(MINIAUDIO_INCLUDE_DIR miniaudio.h REQUIRED)

if(ARC_BUILD_EDITOR)
    find_package(Qt6 CONFIG REQUIRED COMPONENTS Core Gui Widgets)
    qt_standard_project_setup()
endif()

if(ARC_BUILD_EDITOR OR ARC_BUILD_PLAYER)
    find_package(bgfx CONFIG REQUIRED)
endif()

if(ARC_BUILD_PLAYER)
    find_package(SDL3 CONFIG REQUIRED)
endif()

add_subdirectory(src/ArcCore)
add_subdirectory(src/ArcAI)
if(ARC_BUILD_EDITOR OR ARC_BUILD_PLAYER OR ARC_BUILD_TESTS)
    add_subdirectory(src/ArcAISample)
endif()
add_subdirectory(src/ArcProject)
add_subdirectory(src/ArcAssets)
add_subdirectory(src/ArcPhysics)
add_subdirectory(src/ArcAudio)
add_subdirectory(src/ArcScripting)
add_subdirectory(src/ArcExport)

if(ARC_BUILD_EDITOR OR ARC_BUILD_TESTS)
    add_subdirectory(src/ArcEditorServices)
endif()

if(ARC_BUILD_EDITOR OR ARC_BUILD_PLAYER)
    add_subdirectory(src/ArcRenderer)
endif()

if(ARC_BUILD_EDITOR)
    add_subdirectory(src/ArcEditor)
endif()

if(ARC_BUILD_PLAYER)
    add_subdirectory(src/ArcPlayer)
endif()

if(ARC_BUILD_TESTS)
    include(CTest)
    enable_testing()
    find_package(Catch2 3 CONFIG REQUIRED)
    add_subdirectory(tests)
endif()
