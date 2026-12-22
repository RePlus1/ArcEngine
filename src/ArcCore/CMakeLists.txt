add_library(ArcCore STATIC
    Application.cpp
    AtomicFile.cpp
    Prefab.cpp
    BuildInfo.cpp
    Event.cpp
    InputState.cpp
    InputMapping.cpp
    GameUi.cpp
    Scene.cpp
    SceneSerializer.cpp
    Uuid.cpp
)

add_library(Arc::Core ALIAS ArcCore)

set_property(SOURCE BuildInfo.cpp APPEND PROPERTY COMPILE_DEFINITIONS
    ARC_ENGINE_VERSION="${PROJECT_VERSION}")

set_target_properties(ArcCore PROPERTIES
    AUTOMOC OFF
    AUTOUIC OFF
    AUTORCC OFF
)

target_include_directories(ArcCore
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(ArcCore
    PRIVATE
        nlohmann_json::nlohmann_json
    PUBLIC
        glm::glm
        spdlog::spdlog
)

target_compile_features(ArcCore PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(ArcCore PRIVATE /W4 /permissive-)
else()
    target_compile_options(ArcCore PRIVATE -Wall -Wextra -Wpedantic)
endif()
