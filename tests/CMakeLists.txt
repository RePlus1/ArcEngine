add_executable(ArcTests
    ApplicationTests.cpp
    AssetCacheTests.cpp
    AssetDatabaseSerializerTests.cpp
    AssetDependencyTests.cpp
    AssetFileOperationsTests.cpp
    AssetImporterTests.cpp
    AssetImportQueueTests.cpp
    AssetMetadataSerializerTests.cpp
    AssetPipelineTests.cpp
    AssetRegistryTests.cpp
    AssetScannerTests.cpp
    CoreTests.cpp
    AIProviderTests.cpp
    ModelTests.cpp
    EditorCommandTests.cpp
    EventTests.cpp
    InputMappingTests.cpp
    PhysicsAudioTests.cpp
    ScenePhysicsLifecycleTests.cpp
    ScenePrefabTests.cpp
    UiSaveTests.cpp
    WindowsExportTests.cpp
    EscapeGameTests.cpp
    EditorServicesTests.cpp
    ProjectTests.cpp
    ProjectIsolationTests.cpp
    ProjectScriptRuntimeTests.cpp
    SceneTests.cpp
    SceneSerializerTests.cpp
    ScriptEngineTests.cpp
    ScriptParameterSchemaTests.cpp
)

# This translation unit combines the model/animation template-heavy suites.
set_source_files_properties(ModelTests.cpp PROPERTIES
    COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:MSVC>:/bigobj>")

set_target_properties(ArcTests PROPERTIES
    AUTOMOC OFF
    AUTOUIC OFF
    AUTORCC OFF
)

target_compile_definitions(ArcTests
    PRIVATE
        ARC_TEST_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
)

target_link_libraries(ArcTests
    PRIVATE
        Arc::Assets
        Arc::Core
        Arc::AISample
        Arc::EditorServices
        Arc::Project
        Arc::Scripting
        Arc::Physics
        Arc::Audio
        Arc::Export
        Catch2::Catch2WithMain
)

target_compile_definitions(ArcTests PRIVATE
    ARC_TEST_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
)

include(Catch)
# POST_BUILD shares a single output across configurations and relinks on every switch.
catch_discover_tests(ArcTests DISCOVERY_MODE PRE_TEST)

if(ARC_BUILD_EDITOR)
    # AssetsPanel calls the same external script opener as ArcEditor.
    # ArcTests does not compile ConsolePanel, which normally includes this file.
    set_source_files_properties(${PROJECT_SOURCE_DIR}/src/ArcEditor/EditorSettingsDialog.inl PROPERTIES LANGUAGE CXX)
    target_sources(ArcTests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/ArcEditor/EditorSettingsDialog.inl
        AssetThumbnailTests.cpp
        InspectorPanelTests.cpp
        ${PROJECT_SOURCE_DIR}/src/ArcEditor/AssetThumbnailService.cpp
        ${PROJECT_SOURCE_DIR}/src/ArcEditor/InspectorPanel.cpp
        ${PROJECT_SOURCE_DIR}/src/ArcEditor/AssetsPanel.cpp
    )
    target_include_directories(ArcTests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/ArcEditor
    )
    target_link_libraries(ArcTests PRIVATE
        Qt6::Gui
        Qt6::Widgets
        bgfx::bimg
        bgfx::bimg_decode
        bgfx::bimg_encode
    )
endif()
