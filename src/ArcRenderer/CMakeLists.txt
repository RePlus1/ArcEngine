add_library(ArcRenderer STATIC
    Renderer.cpp
)

add_library(Arc::Renderer ALIAS ArcRenderer)

if(NOT TARGET bgfx::shaderc)
    message(FATAL_ERROR "ArcRenderer requires the bgfx tools feature for shaderc")
endif()

set(ARC_SHADER_SOURCE_DIR "${PROJECT_SOURCE_DIR}/assets/shaders")
set(ARC_SHADER_OUTPUT_DIR "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>/shaders")
set(ARC_SHADER_VARYING_DEF "${ARC_SHADER_SOURCE_DIR}/varying.def.sc")
set(ARC_VERTEX_SHADER "${ARC_SHADER_SOURCE_DIR}/vs_triangle.sc")
set(ARC_FRAGMENT_SHADER "${ARC_SHADER_SOURCE_DIR}/fs_triangle.sc")
set(ARC_SPRITE_VERTEX_SHADER "${ARC_SHADER_SOURCE_DIR}/vs_sprite.sc")
set(ARC_SPRITE_FRAGMENT_SHADER "${ARC_SHADER_SOURCE_DIR}/fs_sprite.sc")
set(ARC_VERTEX_SHADER_BINARY "${ARC_SHADER_OUTPUT_DIR}/vs_triangle.bin")
set(ARC_FRAGMENT_SHADER_BINARY "${ARC_SHADER_OUTPUT_DIR}/fs_triangle.bin")
set(ARC_SPRITE_VERTEX_SHADER_BINARY "${ARC_SHADER_OUTPUT_DIR}/vs_sprite.bin")
set(ARC_SPRITE_FRAGMENT_SHADER_BINARY "${ARC_SHADER_OUTPUT_DIR}/fs_sprite.bin")

add_custom_command(
    OUTPUT
        "${ARC_VERTEX_SHADER_BINARY}"
        "${ARC_FRAGMENT_SHADER_BINARY}"
        "${ARC_SPRITE_VERTEX_SHADER_BINARY}"
        "${ARC_SPRITE_FRAGMENT_SHADER_BINARY}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${ARC_SHADER_OUTPUT_DIR}"
    COMMAND bgfx::shaderc
        -f "${ARC_VERTEX_SHADER}"
        -o "${ARC_VERTEX_SHADER_BINARY}"
        --platform windows
        --type vertex
        --profile s_5_0
        --varyingdef "${ARC_SHADER_VARYING_DEF}"
        -i "${BGFX_SHADER_INCLUDE_PATH}"
        --Werror
    COMMAND bgfx::shaderc
        -f "${ARC_FRAGMENT_SHADER}"
        -o "${ARC_FRAGMENT_SHADER_BINARY}"
        --platform windows
        --type fragment
        --profile s_5_0
        --varyingdef "${ARC_SHADER_VARYING_DEF}"
        -i "${BGFX_SHADER_INCLUDE_PATH}"
        --Werror
    COMMAND bgfx::shaderc
        -f "${ARC_SPRITE_VERTEX_SHADER}"
        -o "${ARC_SPRITE_VERTEX_SHADER_BINARY}"
        --platform windows
        --type vertex
        --profile s_5_0
        --varyingdef "${ARC_SHADER_VARYING_DEF}"
        -i "${BGFX_SHADER_INCLUDE_PATH}"
        --Werror
    COMMAND bgfx::shaderc
        -f "${ARC_SPRITE_FRAGMENT_SHADER}"
        -o "${ARC_SPRITE_FRAGMENT_SHADER_BINARY}"
        --platform windows
        --type fragment
        --profile s_5_0
        --varyingdef "${ARC_SHADER_VARYING_DEF}"
        -i "${BGFX_SHADER_INCLUDE_PATH}"
        --Werror
    DEPENDS
        "${ARC_VERTEX_SHADER}"
        "${ARC_FRAGMENT_SHADER}"
        "${ARC_SPRITE_VERTEX_SHADER}"
        "${ARC_SPRITE_FRAGMENT_SHADER}"
        "${ARC_SHADER_VARYING_DEF}"
        "${ARC_SHADER_SOURCE_DIR}/lighting.sh"
    COMMENT "Compiling ArcEngine Direct3D 11 shaders"
    VERBATIM
)

add_custom_target(ArcShaders
    DEPENDS
        "${ARC_VERTEX_SHADER_BINARY}"
        "${ARC_FRAGMENT_SHADER_BINARY}"
        "${ARC_SPRITE_VERTEX_SHADER_BINARY}"
        "${ARC_SPRITE_FRAGMENT_SHADER_BINARY}"
)

set_target_properties(ArcRenderer PROPERTIES
    AUTOMOC OFF
    AUTOUIC OFF
    AUTORCC OFF
)

target_include_directories(ArcRenderer
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(ArcRenderer
    PRIVATE
        Arc::Core
        Arc::Assets
        bgfx::bimg_decode
        bgfx::bgfx
)

target_compile_features(ArcRenderer PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(ArcRenderer PRIVATE /W4 /permissive-)
else()
    target_compile_options(ArcRenderer PRIVATE -Wall -Wextra -Wpedantic)
endif()

set(ARC_MODEL_SHADER_OUTPUTS)
foreach(mesh_kind IN ITEMS mesh skinned_mesh)
foreach(kind IN ITEMS vs fs)
    if(kind STREQUAL "vs")
        set(stage vertex)
    else()
        set(stage fragment)
    endif()
    set(output "${ARC_SHADER_OUTPUT_DIR}/${kind}_${mesh_kind}.bin")
    add_custom_command(OUTPUT "${output}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${ARC_SHADER_OUTPUT_DIR}"
        COMMAND bgfx::shaderc -f "${ARC_SHADER_SOURCE_DIR}/${kind}_${mesh_kind}.sc" -o "${output}"
            --platform windows --type ${stage} --profile s_5_0
            --varyingdef "${ARC_SHADER_VARYING_DEF}" -i "${BGFX_SHADER_INCLUDE_PATH}" --Werror
        DEPENDS "${ARC_SHADER_SOURCE_DIR}/${kind}_${mesh_kind}.sc" "${ARC_SHADER_VARYING_DEF}" "${ARC_SHADER_SOURCE_DIR}/lighting.sh"
        VERBATIM)
    list(APPEND ARC_MODEL_SHADER_OUTPUTS "${output}")
endforeach()
endforeach()
add_custom_target(ArcModelShaders DEPENDS ${ARC_MODEL_SHADER_OUTPUTS})
add_dependencies(ArcRenderer ArcModelShaders)
