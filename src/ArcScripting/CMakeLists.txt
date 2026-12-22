add_library(ArcScripting STATIC
    ProjectScriptRuntime.cpp
    ScriptParameterSchema.cpp
    ScriptEngine.cpp
)

add_library(Arc::Scripting ALIAS ArcScripting)

set_target_properties(ArcScripting PROPERTIES
    AUTOMOC OFF
    AUTOUIC OFF
    AUTORCC OFF
)

target_include_directories(ArcScripting
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(ArcScripting
    PUBLIC
        Arc::Core
    PRIVATE
        Arc::Physics
        Arc::Audio
        Arc::Assets
        Arc::Project
        lua
        sol2::sol2
)

target_compile_features(ArcScripting PUBLIC cxx_std_20)

if(MSVC)
    set_source_files_properties(ScriptEngine.cpp PROPERTIES COMPILE_OPTIONS /bigobj)
    target_compile_options(ArcScripting PRIVATE /W4 /permissive-)
else()
    target_compile_options(ArcScripting PRIVATE -Wall -Wextra -Wpedantic)
endif()
