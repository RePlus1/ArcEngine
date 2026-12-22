add_executable(ArcPlayer WIN32
    main.cpp
    PlayerLogging.cpp
    SdlEventTranslator.cpp
)

set(ARC_PLAYER_PROJECT_SOURCE "${PROJECT_SOURCE_DIR}/examples/SampleGame")
set(ARC_PLAYER_PROJECT_OUTPUT
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>/project/SampleGame.arcproj")
file(GLOB_RECURSE ARC_PLAYER_PROJECT_INPUTS CONFIGURE_DEPENDS
    "${ARC_PLAYER_PROJECT_SOURCE}/Assets/*")

add_custom_command(
    OUTPUT "${ARC_PLAYER_PROJECT_OUTPUT}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory
        "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>/project"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${ARC_PLAYER_PROJECT_SOURCE}/SampleGame.arcproj"
        "${ARC_PLAYER_PROJECT_OUTPUT}"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${ARC_PLAYER_PROJECT_SOURCE}/Assets"
        "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>/project/Assets"
    COMMAND "${CMAKE_COMMAND}" -E make_directory
        "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>/project/Settings"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${ARC_PLAYER_PROJECT_SOURCE}/Settings/Input.json"
        "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>/project/Settings/Input.json"
    DEPENDS
        "${ARC_PLAYER_PROJECT_SOURCE}/SampleGame.arcproj"
        ${ARC_PLAYER_PROJECT_INPUTS}
        "${ARC_PLAYER_PROJECT_SOURCE}/Settings/Input.json"
    COMMENT "Copying the ArcPlayer sample project"
    VERBATIM
)

add_custom_target(ArcPlayerProject DEPENDS "${ARC_PLAYER_PROJECT_OUTPUT}")
add_dependencies(ArcPlayer ArcShaders ArcPlayerProject)
add_custom_command(TARGET ArcPlayer POST_BUILD
    COMMAND "${CMAKE_COMMAND}"
        "-DPLAYER=$<TARGET_FILE:ArcPlayer>" "-DCONFIG=$<CONFIG>"
        "-DENGINE_VERSION=${PROJECT_VERSION}" "-DOUTPUT=$<TARGET_FILE_DIR:ArcPlayer>/ArcPlayer.runtime.json"
        -P "${PROJECT_SOURCE_DIR}/cmake/WritePlayerRuntime.cmake"
    VERBATIM)

set_target_properties(ArcPlayer PROPERTIES
    AUTOMOC OFF
    AUTOUIC OFF
    AUTORCC OFF
)

target_link_libraries(ArcPlayer
    PRIVATE
        Arc::Assets
        Arc::Core
        Arc::AISample
        Arc::Project
        Arc::Renderer
        Arc::Scripting
        bgfx::bimg
        bgfx::bimg_decode
        SDL3::SDL3
)

if(MSVC)
    target_compile_options(ArcPlayer PRIVATE /W4 /permissive-)
else()
    target_compile_options(ArcPlayer PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(WIN32 AND TARGET SDL3::SDL3-shared)
    add_custom_command(
        TARGET ArcPlayer
        POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:SDL3::SDL3-shared>"
            "$<TARGET_FILE_DIR:ArcPlayer>"
        VERBATIM
    )
endif()
