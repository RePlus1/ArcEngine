qt_add_executable(ArcEditor
    AssetThumbnailService.cpp
    AssetThumbnailService.h
    AssetsPanel.cpp
    AssetsPanel.h
    BgfxViewport.cpp
    BgfxViewport.h
    ConsolePanel.cpp
    ConsolePanel.h
    DockTitleBar.cpp
    DockTitleBar.h
    EditorRenderContext.cpp
    EditorRenderContext.h
    HierarchyPanel.cpp
    HierarchyPanel.h
    InspectorPanel.cpp
    InspectorPanel.h
    MainWindow.cpp
    MainWindow.h
    main.cpp
)

add_dependencies(ArcEditor ArcShaders)

target_link_libraries(ArcEditor
    PRIVATE
        Arc::Assets
        Arc::Core
        Arc::AISample
        Arc::EditorServices
        Arc::Project
        Arc::Renderer
        Arc::Scripting
        Arc::Export
        bgfx::bimg
        bgfx::bimg_decode
        bgfx::bimg_encode
        Qt6::Widgets
)

set_target_properties(ArcEditor PROPERTIES
    WIN32_EXECUTABLE ON
)

if(WIN32 AND TARGET Qt6::QWindowsIntegrationPlugin)
    add_custom_command(
        TARGET ArcEditor
        POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory
            "$<TARGET_FILE_DIR:ArcEditor>/platforms"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:Qt6::QWindowsIntegrationPlugin>"
            "$<TARGET_FILE_DIR:ArcEditor>/platforms"
        VERBATIM
    )
endif()
