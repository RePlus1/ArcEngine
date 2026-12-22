add_library(ArcEditorServices STATIC
    EditorCommand.cpp
    EditorServices.cpp
    Reflection.cpp
    SceneCommands.cpp
)

add_library(Arc::EditorServices ALIAS ArcEditorServices)

set_target_properties(ArcEditorServices PROPERTIES
    AUTOMOC OFF
    AUTOUIC OFF
    AUTORCC OFF
)

target_include_directories(ArcEditorServices
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(ArcEditorServices
    PUBLIC
        Arc::Core
    PRIVATE
        Arc::Assets
        Arc::Project
        Arc::Scripting
)
target_compile_features(ArcEditorServices PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(ArcEditorServices PRIVATE /W4 /permissive-)
else()
    target_compile_options(ArcEditorServices PRIVATE -Wall -Wextra -Wpedantic)
endif()
