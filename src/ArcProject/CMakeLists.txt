add_library(ArcProject STATIC
    Project.cpp
    ProjectContext.cpp
    ProjectSerializer.cpp
    ProjectService.cpp
    ProjectSaveStore.cpp
    PlayerPackage.cpp
)

add_library(Arc::Project ALIAS ArcProject)

set_target_properties(ArcProject PROPERTIES
    AUTOMOC OFF
    AUTOUIC OFF
    AUTORCC OFF
)

target_include_directories(ArcProject
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(ArcProject
    PUBLIC Arc::Core
    PRIVATE nlohmann_json::nlohmann_json
)

target_compile_features(ArcProject PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(ArcProject PRIVATE /W4 /permissive-)
else()
    target_compile_options(ArcProject PRIVATE -Wall -Wextra -Wpedantic)
endif()
